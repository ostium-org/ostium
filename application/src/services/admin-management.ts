import { ApiError, request, type UserRole } from '@/services/api';
import { getSupabase } from '@/services/supabase';

export type AdminProfile = {
  id: string;
  full_name: string | null;
  role: UserRole;
  is_active: boolean;
};

export async function listProfiles(): Promise<AdminProfile[]> {
  const client = await getSupabase();
  const { data, error } = await client
    .from('profiles')
    .select('id, full_name, role, is_active')
    .order('full_name', { ascending: true, nullsFirst: false })
    .order('id', { ascending: true });

  if (error) {
    throw new ApiError('request-failed', 'Could not load the user list.');
  }

  return data ?? [];
}

export async function updateUserRole(id: string, role: UserRole): Promise<void> {
  await request(`/api/v1/auth/users/${encodeURIComponent(id)}/role`, {
    method: 'POST',
    body: { role },
  });
}
